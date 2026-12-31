// 拾景 WIC 解码器实现（仅使用 Windows 自带 WIC / COM，不使用 WinRT）。
//
// 实现要点 / 取舍：
//  * 格式识别（probeFormat）只读文件头（最多 512 字节），按内容嗅探；未知内容返回 Other。
//  * 方向：优先用 WIC 元数据查询（JPEG 的 /app1/ifd/{ushort=274}、/ifd/{ushort=274}，
//    PNG 的 /eXIf/ifd/{ushort=274} 等），失败再用自带的 EXIF/TIFF 解析（JPEG APP1、PNG eXIf、
//    TIFF IFD0、WebP EXIF）。始终对解码器返回的原始帧应用变换，不依赖解码器自动转正。
//  * 方向变换用两级 IWICBitmapFlipRotator：先纯旋转、再水平镜像。EXIF 1..8 映射到
//    (旋转 0/90/180/270, 是否镜像) 两张表，规避组合 enum 的先后顺序歧义。
//  * 输出统一为 32bppPBGRA（由 WIC FormatConverter 完成预乘）。
//  * Fit：先尝试 IWICBitmapSourceTransform::GetClosestSize + CopyPixels，让 JPEG 解码器做
//    DCT 缩放（快路径；结果仍是原始方向，随后 FormatConverter → 缩放 → FlipRotator）。
//    快路径不适用（解码器没有更小尺寸 / 中间缓冲超限 / 任一步失败）时退回可靠管线：
//      - 源不含 alpha 且需要缩放：Scaler(原生格式) → FlipRotator → FormatConverter；
//      - 源含 alpha 或上面失败：FormatConverter(PBGRA，先预乘) → FlipRotator → Scaler
//        （保证半透明边缘不会被当成直通 alpha 错误插值）。
//  * 预乘 alpha 源的缩放用 WICBitmapInterpolationModeLinear（凸组合保持 RGB<=A）；
//    无 alpha 源才用 HighQualityCubic（失败回退 Fant）。
//  * 容器完整性：JPEG 顺序解析标记直到真正的 EOI；PNG 逐块检查边界并要求完整 IEND
//    （CRC 不单独校验，交给 WIC）；其它容器依赖 WIC。完整性校验在 WIC 解码前进行。
//  * 所有像素尺寸都经过受检乘法与上限检查；预算内的 Detail 才按原图分配。
//  * DecodeQuality::Preview 按 Fit 语义处理，结果 quality 报 Fit（接口只定义了 Fit/Detail 语义）。

#if defined(__has_include)
#  if __has_include("pch.h")
#    include "pch.h" // App 工程中必须是第一个 include，以满足 PrecompiledHeader=Use
#  endif
#endif

#include "WicDecoder.h"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace shijing::imaging {
namespace {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

constexpr std::uint32_t kMaxSourceDimension = 1u << 20; // 1,048,576 像素/边
constexpr std::uint64_t kMaxIntermediatePixels = 64'000'000;
constexpr std::uint64_t kMaxIntermediateBytes = 512ull * 1024 * 1024;
constexpr std::size_t kReadChunk = 64 * 1024;
constexpr std::size_t kHeadBytes = 512;
constexpr std::size_t kMaxPngExifChunk = 1u << 20;

double MsBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

// ---- 错误 -----------------------------------------------------------------

ViewerError MakeError(ViewerError::Code code, const wchar_t* title, std::wstring message) {
    ViewerError e;
    e.code = code;
    e.title = title;
    e.message = std::move(message);
    return e;
}

ViewerError CancelledError() {
    return MakeError(ViewerError::Code::Unknown, L"已取消", L"已取消");
}

ViewerError OutOfMemoryError() {
    return MakeError(ViewerError::Code::OutOfMemory, L"内存不足",
                     L"内存不足，无法完成图片解码。请关闭其他程序后重试，或改用更小的预览尺寸。");
}

ViewerError::Code CodeFromWin32(DWORD err) {
    switch (err) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_INVALID_DRIVE:
            return ViewerError::Code::NotFound;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
            return ViewerError::Code::AccessDenied;
        case ERROR_NOT_READY:
        case ERROR_DEV_NOT_EXIST:
        case ERROR_BAD_NETPATH:
        case ERROR_NETWORK_UNREACHABLE:
        case ERROR_HOST_UNREACHABLE:
        case ERROR_NETNAME_DELETED:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_DEVICE_NOT_CONNECTED:
        case ERROR_REM_NOT_LIST:
        case ERROR_BAD_NET_RESP:
            return ViewerError::Code::Offline;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
            return ViewerError::Code::OutOfMemory;
        case ERROR_CRC:
        case ERROR_IO_DEVICE:
            return ViewerError::Code::DecodeFailed;
        default:
            return ViewerError::Code::Unknown;
    }
}

std::wstring Win32Detail(DWORD err) {
    return L"（系统错误码 " + std::to_wstring(static_cast<unsigned long>(err)) + L"）";
}

ViewerError OpenError(DWORD err, const std::wstring& path) {
    switch (CodeFromWin32(err)) {
        case ViewerError::Code::NotFound:
            return MakeError(ViewerError::Code::NotFound, L"无法打开文件",
                             L"找不到文件：" + path + L"。请确认文件是否已被移动或删除。");
        case ViewerError::Code::AccessDenied:
            return MakeError(ViewerError::Code::AccessDenied, L"无法打开文件",
                             L"没有权限读取该文件：" + path + L"。请检查文件权限，或文件是否被其他程序独占打开。");
        case ViewerError::Code::Offline:
            return MakeError(ViewerError::Code::Offline, L"无法打开文件",
                             L"文件所在的网络位置或设备当前不可用：" + path + L"。请检查连接后重试。");
        case ViewerError::Code::OutOfMemory:
            return OutOfMemoryError();
        default:
            return MakeError(ViewerError::Code::Unknown, L"无法打开文件",
                             L"无法打开文件：" + path + Win32Detail(err) + L"。");
    }
}

ViewerError ReadError(DWORD err, const std::wstring& path) {
    switch (CodeFromWin32(err)) {
        case ViewerError::Code::NotFound:
        case ViewerError::Code::AccessDenied:
        case ViewerError::Code::Offline:
        case ViewerError::Code::OutOfMemory:
            return OpenError(err, path);
        default:
            return MakeError(ViewerError::Code::DecodeFailed, L"读取文件失败",
                             L"读取文件内容失败，文件可能已损坏，或所在设备/网络位置不可用" + Win32Detail(err) + L"。");
    }
}

ViewerError ErrorFromHr(HRESULT hr, ImageFormat format) {
    if (hr == E_OUTOFMEMORY || hr == WINCODEC_ERR_INSUFFICIENTBUFFER) return OutOfMemoryError();
    if (hr == E_ACCESSDENIED) {
        return MakeError(ViewerError::Code::AccessDenied, L"无法访问文件", L"没有权限读取该文件。");
    }
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        const DWORD e = HRESULT_CODE(hr);
        switch (CodeFromWin32(e)) {
            case ViewerError::Code::NotFound:
                return MakeError(ViewerError::Code::NotFound, L"无法打开文件", L"找不到文件，或文件的路径无效。");
            case ViewerError::Code::AccessDenied:
                return MakeError(ViewerError::Code::AccessDenied, L"无法访问文件", L"没有权限读取该文件。");
            case ViewerError::Code::Offline:
                return MakeError(ViewerError::Code::Offline, L"设备不可用",
                                 L"文件所在的网络位置或设备当前不可用，请检查连接后重试。");
            case ViewerError::Code::OutOfMemory:
                return OutOfMemoryError();
            default:
                break;
        }
    }
    switch (hr) {
        case WINCODEC_ERR_COMPONENTNOTFOUND:
        case WINCODEC_ERR_COMPONENTINITIALIZEFAILURE:
            return MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                             std::wstring(L"系统中没有可用的 ") + formatDisplayName(format) +
                                 L" 解码组件，无法打开此文件。");
        case WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT:
        case WINCODEC_ERR_UNSUPPORTEDOPERATION:
        case WINCODEC_ERR_UNSUPPORTEDVERSION:
            return MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                             L"当前系统不支持该图片的编码方式，无法解码。");
        case WINCODEC_ERR_UNKNOWNIMAGEFORMAT:
        case WINCODEC_ERR_BADIMAGE:
        case WINCODEC_ERR_BADHEADER:
        case WINCODEC_ERR_FRAMEMISSING:
        case WINCODEC_ERR_UNEXPECTEDMETADATATYPE:
        case WINCODEC_ERR_VALUEOUTOFRANGE:
            return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                             L"图片数据已损坏或不完整，无法解码。");
        case E_INVALIDARG:
            return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                             L"图片数据或尺寸参数无效，无法解码。");
        case CO_E_NOTINITIALIZED:
            return MakeError(ViewerError::Code::Unknown, L"解码失败",
                             L"解码线程尚未初始化 COM，无法调用 Windows 图像组件。");
        default:
            break;
    }
    wchar_t hex[16] = {};
    swprintf_s(hex, L"%08X", static_cast<unsigned>(hr));
    return MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                     std::wstring(L"图片解码失败（错误 0x") + hex + L"）。");
}

// ---- 文件读取 -------------------------------------------------------------

class FileHandle {
public:
    FileHandle() = default;
    ~FileHandle() { Close(); }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;

    bool Open(const std::wstring& path, DWORD* lastError) {
        Close();
        handle_ = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            if (lastError) *lastError = GetLastError();
            return false;
        }
        return true;
    }

    bool Size(std::uint64_t* out) const {
        LARGE_INTEGER li{};
        if (!GetFileSizeEx(handle_, &li) || li.QuadPart < 0) return false;
        *out = static_cast<std::uint64_t>(li.QuadPart);
        return true;
    }

    // 从 offset 读 bytes 字节到 dst；*got 为实际读到的字节数。返回是否读满。
    bool ReadAt(std::uint64_t offset, void* dst, std::size_t bytes, std::size_t* got) const {
        if (got) *got = 0;
        auto* out = static_cast<std::uint8_t*>(dst);
        std::size_t done = 0;
        while (done < bytes) {
            LARGE_INTEGER pos{};
            pos.QuadPart = static_cast<LONGLONG>(offset + done);
            if (!SetFilePointerEx(handle_, pos, nullptr, FILE_BEGIN)) break;
            const DWORD want = static_cast<DWORD>(std::min<std::size_t>(bytes - done, 1u << 20));
            DWORD now = 0;
            if (!ReadFile(handle_, out + done, want, &now, nullptr)) break;
            if (now == 0) break;
            done += now;
        }
        if (got) *got = done;
        return done == bytes;
    }

    bool ReadExact(std::uint64_t offset, void* dst, std::size_t bytes) const {
        std::size_t got = 0;
        return ReadAt(offset, dst, bytes, &got) && got == bytes;
    }

private:
    void Close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

// 带 64KB 缓冲的顺序读取器（支持在文件大小范围内 seek，用于回退到标记起点）。
class SequentialReader {
public:
    SequentialReader(const FileHandle& file, std::uint64_t size)
        : file_(file), size_(size), buffer_(kReadChunk) {}

    std::uint64_t Position() const { return pos_; }
    bool Seek(std::uint64_t p) {
        if (p > size_) return false;
        pos_ = p;
        return true;
    }
    bool Skip(std::uint64_t n) {
        if (n > size_ - pos_) return false;
        pos_ += n;
        return true;
    }
    bool ReadByte(std::uint8_t& value) {
        if (pos_ >= size_) return false;
        if (!Buffered()) return false;
        value = buffer_[static_cast<std::size_t>(pos_ - bufStart_)];
        ++pos_;
        return true;
    }
    bool ReadExact(void* dst, std::size_t n) {
        auto* out = static_cast<std::uint8_t*>(dst);
        while (n > 0) {
            if (pos_ >= size_) return false;
            if (!Buffered()) return false;
            const std::size_t avail = static_cast<std::size_t>(bufStart_ + bufLen_ - pos_);
            const std::size_t take = std::min(avail, n);
            std::memcpy(out, buffer_.data() + static_cast<std::size_t>(pos_ - bufStart_), take);
            pos_ += take;
            out += take;
            n -= take;
        }
        return true;
    }

private:
    bool Buffered() {
        if (pos_ >= bufStart_ && pos_ < bufStart_ + bufLen_) return true;
        return Fill();
    }
    bool Fill() {
        bufStart_ = pos_;
        const std::uint64_t remain = size_ - pos_;
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(remain, kReadChunk));
        bufLen_ = 0;
        if (want == 0) return false;
        std::size_t got = 0;
        file_.ReadAt(pos_, buffer_.data(), want, &got);
        bufLen_ = got;
        return got != 0;
    }

    const FileHandle& file_;
    std::uint64_t size_ = 0;
    std::uint64_t pos_ = 0;
    std::uint64_t bufStart_ = 0;
    std::size_t bufLen_ = 0;
    std::vector<std::uint8_t> buffer_;
};

// ---- 容器嗅探 -------------------------------------------------------------

std::uint16_t Rd16(const std::uint8_t* p, bool little) {
    return little ? static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8))
                  : static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::uint32_t Rd32(const std::uint8_t* p, bool little) {
    if (little) {
        return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
               (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
    }
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

ImageFormat SniffFormat(const std::uint8_t* b, std::size_t n) {
    if (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return ImageFormat::Jpeg;
    static const std::uint8_t kPng[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (n >= 8 && std::memcmp(b, kPng, 8) == 0) return ImageFormat::Png;
    if (n >= 2 && b[0] == 'B' && b[1] == 'M') return ImageFormat::Bmp;
    if (n >= 6 && (std::memcmp(b, "GIF87a", 6) == 0 || std::memcmp(b, "GIF89a", 6) == 0)) {
        return ImageFormat::Gif;
    }
    if (n >= 4 && ((b[0] == 'I' && b[1] == 'I' && b[2] == 0x2A && b[3] == 0x00) ||
                   (b[0] == 'M' && b[1] == 'M' && b[2] == 0x00 && b[3] == 0x2A))) {
        return ImageFormat::Tiff;
    }
    if (n >= 4 && b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x01 && b[3] == 0x00) {
        return ImageFormat::Ico;
    }
    if (n >= 12 && std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0) {
        return ImageFormat::WebP;
    }
    if (n >= 12 && std::memcmp(b + 4, "ftyp", 4) == 0) {
        const auto brandIs = [&](std::size_t off, const char* s) {
            return off + 4 <= n && std::memcmp(b + off, s, 4) == 0;
        };
        bool avif = false;
        bool heif = false;
        const auto classify = [&](std::size_t off) {
            if (brandIs(off, "avif") || brandIs(off, "avis")) {
                avif = true;
                return;
            }
            if (brandIs(off, "heic") || brandIs(off, "heix") || brandIs(off, "hevc") ||
                brandIs(off, "hevx") || brandIs(off, "heim") || brandIs(off, "heis") ||
                brandIs(off, "hevm") || brandIs(off, "hevs") || brandIs(off, "mif1") ||
                brandIs(off, "msf1")) {
                heif = true;
            }
        };
        classify(8); // major brand
        const std::uint32_t boxSize = Rd32(b, false);
        std::size_t boxEnd = n;
        if (boxSize >= 16 && static_cast<std::size_t>(boxSize) < boxEnd) boxEnd = boxSize;
        for (std::size_t off = 16; off + 4 <= boxEnd; off += 4) classify(off); // compatible brands
        if (avif) return ImageFormat::Avif;
        if (heif) return ImageFormat::Heif;
        return ImageFormat::Other;
    }
    return ImageFormat::Other;
}

// ---- EXIF 方向解析 --------------------------------------------------------

int OrientationFromIfdEntries(const std::uint8_t* entries, std::size_t count, bool little) {
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* e = entries + i * 12;
        const std::uint16_t tag = Rd16(e, little);
        if (tag != 0x0112) continue;
        const std::uint16_t type = Rd16(e + 2, little);
        if (type != 3) return 0; // SHORT
        const std::uint32_t cnt = Rd32(e + 4, little);
        if (cnt < 1) return 0;
        const std::uint16_t v = Rd16(e + 8, little);
        return (v >= 1 && v <= 8) ? static_cast<int>(v) : 0;
    }
    return 0;
}

// data 指向 TIFF 头（"II*\0" 或 "MM\0*"），可为完整文件或 eXIf 块内容。
int ParseTiffOrientation(const std::uint8_t* data, std::size_t n) {
    if (n < 8) return 0;
    bool little = false;
    if (data[0] == 'I' && data[1] == 'I') {
        little = true;
    } else if (data[0] == 'M' && data[1] == 'M') {
        little = false;
    } else {
        return 0;
    }
    if (Rd16(data + 2, little) != 42) return 0;
    const std::uint32_t ifd = Rd32(data + 4, little);
    const std::size_t base = static_cast<std::size_t>(ifd);
    if (base > n || n - base < 2) return 0;
    const std::uint16_t count = Rd16(data + base, little);
    const std::size_t avail = (n - base - 2) / 12;
    const std::size_t use = std::min<std::size_t>(count, avail);
    return OrientationFromIfdEntries(data + base + 2, use, little);
}

int ReadTiffOrientation(const FileHandle& file, std::uint64_t fileSize) {
    std::uint8_t head[8];
    if (fileSize < 8 || !file.ReadExact(0, head, 8)) return 0;
    bool little = false;
    if (head[0] == 'I' && head[1] == 'I') {
        little = true;
    } else if (head[0] == 'M' && head[1] == 'M') {
        little = false;
    } else {
        return 0;
    }
    if (Rd16(head + 2, little) != 42) return 0;
    const std::uint32_t ifd = Rd32(head + 4, little);
    if (static_cast<std::uint64_t>(ifd) + 2 > fileSize) return 0;
    std::uint8_t countBytes[2];
    if (!file.ReadExact(ifd, countBytes, 2)) return 0;
    const std::uint16_t count = Rd16(countBytes, little);
    const std::uint64_t need = 2 + static_cast<std::uint64_t>(count) * 12;
    if (need > 65536 || static_cast<std::uint64_t>(ifd) + need > fileSize) return 0;
    std::vector<std::uint8_t> entries(static_cast<std::size_t>(need));
    if (!file.ReadExact(ifd, entries.data(), entries.size())) return 0;
    return OrientationFromIfdEntries(entries.data() + 2, count, little);
}

struct JpegScan {
    bool ok = false;        // 结构解析成功
    bool hasEoi = false;    // 找到真正的 EOI 标记
    int orientation = 0;    // 0 表示未找到
};

JpegScan ScanJpeg(const FileHandle& file, std::uint64_t fileSize, bool requireEoi) {
    JpegScan res;
    if (fileSize < 4) return res;
    SequentialReader r(file, fileSize);
    std::uint8_t soi[2];
    if (!r.ReadExact(soi, 2) || soi[0] != 0xFF || soi[1] != 0xD8) return res;

    for (;;) {
        std::uint8_t b = 0;
        if (!r.ReadByte(b)) return res;
        if (b != 0xFF) return res; // 段间出现非标记字节：结构损坏
        do {
            if (!r.ReadByte(b)) return res;
        } while (b == 0xFF);
        const std::uint8_t marker = b;
        if (marker == 0xD9) {
            res.hasEoi = true;
            res.ok = true;
            return res;
        }
        if (marker == 0x00) return res;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue; // 独立标记
        std::uint8_t lenBytes[2];
        if (!r.ReadExact(lenBytes, 2)) return res;
        const std::uint16_t segLen =
            static_cast<std::uint16_t>((static_cast<std::uint16_t>(lenBytes[0]) << 8) | lenBytes[1]);
        if (segLen < 2) return res;
        const std::uint64_t payload = static_cast<std::uint64_t>(segLen - 2);

        if (marker == 0xE1 && payload > 0) {
            std::vector<std::uint8_t> seg(static_cast<std::size_t>(payload));
            if (!r.ReadExact(seg.data(), seg.size())) return res;
            if (seg.size() >= 6 && std::memcmp(seg.data(), "Exif\0\0", 6) == 0 && res.orientation == 0) {
                const int o = ParseTiffOrientation(seg.data() + 6, seg.size() - 6);
                if (o >= 1 && o <= 8) res.orientation = o;
            }
        } else if (marker == 0xDA) {
            if (!r.Skip(payload)) return res;
            if (!requireEoi) {
                res.ok = true;
                return res; // 读元数据时无需扫熵编码数据
            }
            for (;;) {
                std::uint8_t c = 0;
                if (!r.ReadByte(c)) return res; // 熵数据提前结束：截断
                if (c != 0xFF) continue;
                const std::uint64_t ffPos = r.Position() - 1;
                if (!r.ReadByte(c)) return res;
                while (c == 0xFF) {
                    if (!r.ReadByte(c)) return res;
                }
                if (c == 0x00) continue;                 // 字节填充
                if (c >= 0xD0 && c <= 0xD7) continue;    // RST
                if (c == 0xD9) {
                    res.hasEoi = true;
                    res.ok = true;
                    return res;
                }
                // 其它标记（渐进式 JPEG 的后续扫描/DHT 等）：退回标记起点交给外层解析。
                if (!r.Seek(ffPos)) return res;
                break;
            }
        } else {
            if (!r.Skip(payload)) return res;
        }
    }
}

int ReadWebpOrientation(const FileHandle& file, std::uint64_t fileSize) {
    if (fileSize < 12) return 0;
    std::uint8_t head[12];
    if (!file.ReadExact(0, head, 12)) return 0;
    if (std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WEBP", 4) != 0) return 0;
    const std::uint64_t end = std::min<std::uint64_t>(fileSize, 8ull + Rd32(head + 4, true));
    SequentialReader r(file, fileSize);
    std::uint64_t pos = 12;
    while (pos + 8 <= end) {
        if (!r.Seek(pos)) break;
        std::uint8_t ch[8];
        if (!r.ReadExact(ch, 8)) break;
        const std::uint32_t len = Rd32(ch, true);
        const std::uint64_t dataStart = pos + 8;
        if (dataStart + len > end) break;
        if (std::memcmp(ch + 4, "EXIF", 4) == 0 && len > 0) {
            const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(len, kMaxPngExifChunk));
            std::vector<std::uint8_t> data(take);
            if (r.ReadExact(data.data(), take)) {
                const std::uint8_t* p = data.data();
                std::size_t n = take;
                if (n >= 6 && std::memcmp(p, "Exif\0\0", 6) == 0) {
                    p += 6;
                    n -= 6;
                }
                const int o = ParseTiffOrientation(p, n);
                if (o >= 1 && o <= 8) return o;
            }
        }
        pos = dataStart + len + (len & 1u);
    }
    return 0;
}

// ---- PNG 结构/元数据遍历 --------------------------------------------------

struct PngInfo {
    bool valid = false;    // IHDR 已解析且合法
    bool complete = false; // 完整走到了 IEND，且所有块边界都在文件内
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint8_t bitDepth = 0;
    std::uint8_t colorType = 0;
    bool hasTrns = false;
    int exifOrientation = 0;
    bool HasAlpha() const { return colorType == 4 || colorType == 6 || hasTrns; }
};

void InspectPng(const FileHandle& file, std::uint64_t fileSize, PngInfo& info) {
    info = PngInfo{};
    SequentialReader r(file, fileSize);
    if (!r.Seek(8)) return;
    bool sawIhdr = false;
    bool sawIend = false;
    bool broken = false;
    while (true) {
        if (r.Position() + 8 > fileSize) {
            broken = true;
            break;
        }
        std::uint8_t hdr[8];
        if (!r.ReadExact(hdr, 8)) {
            broken = true;
            break;
        }
        const std::uint32_t len = Rd32(hdr, false);
        const std::uint8_t* type = hdr + 4;
        if (len > 0x7FFFFFFFu) {
            broken = true;
            break;
        }
        // 数据 + 4 字节 CRC 必须完整落在文件内
        if (static_cast<std::uint64_t>(len) + 4 > fileSize - r.Position()) {
            broken = true;
            break;
        }
        const bool isIhdr = std::memcmp(type, "IHDR", 4) == 0;
        const bool isIend = std::memcmp(type, "IEND", 4) == 0;
        const bool isTrns = std::memcmp(type, "tRNS", 4) == 0;
        const bool isExif = std::memcmp(type, "eXIf", 4) == 0;
        if (isIhdr) {
            if (len != 13 || sawIhdr) {
                broken = true;
                break;
            }
            std::uint8_t d[13];
            if (!r.ReadExact(d, 13)) {
                broken = true;
                break;
            }
            const std::uint32_t w = Rd32(d, false);
            const std::uint32_t h = Rd32(d + 4, false);
            const std::uint8_t depth = d[8];
            const std::uint8_t color = d[9];
            const bool depthOk = depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
            const bool colorOk = color == 0 || color == 2 || color == 3 || color == 4 || color == 6;
            if (w == 0 || h == 0 || !depthOk || !colorOk) {
                broken = true;
                break;
            }
            info.width = w;
            info.height = h;
            info.bitDepth = depth;
            info.colorType = color;
            sawIhdr = true;
            if (!r.Skip(4)) {
                broken = true;
                break;
            }
        } else if (isIend) {
            if (len != 0) {
                broken = true;
                break;
            }
            if (!r.Skip(4)) {
                broken = true;
                break;
            }
            sawIend = true;
            break;
        } else if (isExif) {
            bool dataConsumed = false;
            if (len > 0 && len <= kMaxPngExifChunk) {
                std::vector<std::uint8_t> data(len);
                if (!r.ReadExact(data.data(), len)) {
                    broken = true;
                    break;
                }
                dataConsumed = true;
                const std::uint8_t* p = data.data();
                std::size_t n = data.size();
                if (n >= 6 && std::memcmp(p, "Exif\0\0", 6) == 0) {
                    p += 6;
                    n -= 6;
                }
                if (info.exifOrientation == 0) {
                    const int o = ParseTiffOrientation(p, n);
                    if (o >= 1 && o <= 8) info.exifOrientation = o;
                }
            }
            // 已读走数据时只需跳过 CRC；否则跳过数据 + CRC。
            const std::uint64_t skipBytes = dataConsumed ? 4ull : static_cast<std::uint64_t>(len) + 4;
            if (!r.Skip(skipBytes)) {
                broken = true;
                break;
            }
        } else {
            if (isTrns) info.hasTrns = true;
            if (!r.Skip(static_cast<std::uint64_t>(len) + 4)) {
                broken = true;
                break;
            }
        }
    }
    info.valid = sawIhdr;
    info.complete = sawIhdr && sawIend && !broken;
}

// ---- WIC 辅助 -------------------------------------------------------------

bool PixelFormatHasAlpha(const WICPixelFormatGUID& pf) {
    return IsEqualGUID(pf, GUID_WICPixelFormat32bppBGRA) || IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppPBGRA) || IsEqualGUID(pf, GUID_WICPixelFormat32bppPRGBA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppRGBA) || IsEqualGUID(pf, GUID_WICPixelFormat64bppBGRA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppPRGBA) || IsEqualGUID(pf, GUID_WICPixelFormat64bppPBGRA) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppRGBAHalf) ||
           IsEqualGUID(pf, GUID_WICPixelFormat64bppPRGBAHalf) ||
           IsEqualGUID(pf, GUID_WICPixelFormat128bppRGBAFloat) ||
           IsEqualGUID(pf, GUID_WICPixelFormat128bppPRGBAFloat) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA1010102) ||
           IsEqualGUID(pf, GUID_WICPixelFormat32bppRGBA1010102XR);
}

int PropVarToInt(const PROPVARIANT& pv) {
    switch (pv.vt) {
        case VT_UI1: return static_cast<int>(pv.bVal);
        case VT_UI2: return static_cast<int>(pv.uiVal);
        case VT_UI4: return pv.ulVal <= 0x7FFFFFFFul ? static_cast<int>(pv.ulVal) : 0;
        case VT_I1: return static_cast<int>(pv.cVal);
        case VT_I2: return static_cast<int>(pv.iVal);
        case VT_I4: return static_cast<int>(pv.lVal);
        case VT_UINT: return pv.uintVal <= 0x7FFFFFFFu ? static_cast<int>(pv.uintVal) : 0;
        case VT_INT: return pv.intVal;
        default: return 0;
    }
}

// 查询 WIC 元数据中的 Orientation；按各容器常见路径依次尝试并验证取值 1..8。
int OrientationFromWic(IWICBitmapFrameDecode* frame, ImageFormat format) {
    if (!frame) return 0;
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader)) || !reader) return 0;

    const wchar_t* paths[10] = {};
    int count = 0;
    switch (format) {
        case ImageFormat::Jpeg:
            paths[count++] = L"/app1/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Png:
            paths[count++] = L"/eXIf/ifd/{ushort=274}";
            paths[count++] = L"/eXIf/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Tiff:
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::WebP:
            paths[count++] = L"/EXIF/ifd/{ushort=274}";
            paths[count++] = L"/exif/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            break;
        case ImageFormat::Avif:
        case ImageFormat::Heif:
            paths[count++] = L"/exif/ifd/{ushort=274}";
            paths[count++] = L"/ifd/{ushort=274}";
            paths[count++] = L"/meta/exif/ifd/{ushort=274}";
            break;
        default:
            break;
    }
    if (count < 9) paths[count++] = L"/ifd/{ushort=274}";
    if (count < 10) paths[count++] = L"/app1/ifd/{ushort=274}";

    for (int i = 0; i < count; ++i) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        const HRESULT hr = reader->GetMetadataByName(paths[i], &pv);
        int v = 0;
        if (SUCCEEDED(hr)) v = PropVarToInt(pv);
        PropVariantClear(&pv);
        if (v >= 1 && v <= 8) return v;
    }
    return 0;
}

// 应用 EXIF 方向：先旋转、再把“水平镜像”作为第二级。
// 映射（u,v 为显示坐标，raw(x,y) 为原始帧坐标）：
//   1: raw(u,v)       2: raw(W-1-u,v)    3: raw(W-1-u,H-1-v)  4: raw(u,H-1-v)
//   5: raw(v,u)       6: raw(v,H-1-u)    7: raw(W-1-v,H-1-u)  8: raw(W-1-v,u)
// 注：显示尺寸在 5..8 时与原始宽高互换。
bool ApplyOrientation(IWICImagingFactory* factory, IWICBitmapSource* source, int orientation,
                      ComPtr<IWICBitmapSource>& out) {
    if (!factory || !source) return false;
    int rotation = 0;
    bool flipHorizontal = false;
    switch (orientation) {
        case 2: flipHorizontal = true; break;
        case 3: rotation = 180; break;
        case 4: rotation = 180; flipHorizontal = true; break;
        case 5: rotation = 90; flipHorizontal = true; break;
        case 6: rotation = 90; break;
        case 7: rotation = 270; flipHorizontal = true; break;
        case 8: rotation = 270; break;
        default: break;
    }
    ComPtr<IWICBitmapSource> current(source);
    const auto stage = [&](WICBitmapTransformOptions opt) -> bool {
        ComPtr<IWICBitmapFlipRotator> rotator;
        if (FAILED(factory->CreateBitmapFlipRotator(&rotator)) || !rotator) return false;
        if (FAILED(rotator->Initialize(current.Get(), opt))) return false;
        current = rotator;
        return true;
    };
    if (rotation == 90) {
        if (!stage(WICBitmapTransformRotate90)) return false;
    } else if (rotation == 180) {
        if (!stage(WICBitmapTransformRotate180)) return false;
    } else if (rotation == 270) {
        if (!stage(WICBitmapTransformRotate270)) return false;
    }
    if (flipHorizontal) {
        if (!stage(WICBitmapTransformFlipHorizontal)) return false;
    }
    out = current;
    return true;
}

// 可靠管线 B：frame → FormatConverter(PBGRA) → 方向 → （需要时）Scaler → CopyPixels。
HRESULT DecodeRobust(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, int orientation,
                     std::uint32_t outW, std::uint32_t outH, std::uint32_t sourceW,
                     std::uint32_t sourceH, bool sourceHasAlpha, std::uint32_t outStride,
                     std::uint8_t* outPixels) {
    const bool scaling = (outW != sourceW) || (outH != sourceH);
    const std::uint32_t rawOutW = (orientation >= 5) ? outH : outW;
    const std::uint32_t rawOutH = (orientation >= 5) ? outW : outH;
    const UINT bufferSize = static_cast<UINT>(static_cast<std::uint64_t>(outStride) * outH);

    const auto copyFrom = [&](IWICBitmapSource* src) -> HRESULT {
        return src->CopyPixels(nullptr, outStride, bufferSize, outPixels);
    };

    // 管线 A（省内存，仅无 alpha 源）：原生格式直接缩放 → 方向 → PBGRA。
    if (scaling && !sourceHasAlpha) {
        ComPtr<IWICBitmapScaler> scaler;
        HRESULT hr = factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr)) {
            hr = scaler->Initialize(frame, rawOutW, rawOutH, WICBitmapInterpolationModeHighQualityCubic);
            if (FAILED(hr)) {
                hr = scaler->Initialize(frame, rawOutW, rawOutH, WICBitmapInterpolationModeFant);
            }
        }
        if (SUCCEEDED(hr)) {
            ComPtr<IWICBitmapSource> oriented;
            if (ApplyOrientation(factory, scaler.Get(), orientation, oriented)) {
                ComPtr<IWICFormatConverter> converter;
                hr = factory->CreateFormatConverter(&converter);
                if (SUCCEEDED(hr)) {
                    hr = converter->Initialize(oriented.Get(), GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom);
                }
                if (SUCCEEDED(hr)) {
                    hr = copyFrom(converter.Get());
                    if (SUCCEEDED(hr)) return S_OK;
                }
            }
        }
        // 任何一步失败都继续走管线 B。
    }

    // 管线 B：先预乘转换（保证透明边缘正确），再方向，再缩放。
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return hr;
    hr = converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmapSource> oriented;
    if (!ApplyOrientation(factory, converter.Get(), orientation, oriented)) return E_FAIL;
    ComPtr<IWICBitmapSource> finalSource = oriented;
    if (scaling) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr)) return hr;
        // 预乘 alpha 源用线性插值，避免三次插值过冲破坏 RGB<=A 的预乘不变量。
        const WICBitmapInterpolationMode mode = sourceHasAlpha
            ? WICBitmapInterpolationModeLinear
            : WICBitmapInterpolationModeHighQualityCubic;
        hr = scaler->Initialize(finalSource.Get(), outW, outH, mode);
        if (FAILED(hr)) {
            hr = scaler->Initialize(finalSource.Get(), outW, outH, WICBitmapInterpolationModeFant);
        }
        if (FAILED(hr)) return hr;
        finalSource = scaler;
    }
    return copyFrom(finalSource.Get());
}

enum class FastResult { Ok, NotApplicable, OutOfMemory, Cancelled };

// Fit 快路径：让解码器（典型为 JPEG）用 IWICBitmapSourceTransform 直接解出较小的中间图。
// 输出尺寸已按方向换算成原始帧空间的 rawOutW × rawOutH；中间图尺寸 cw × ch 必须
// 不小于请求且严格小于原图（确实省了工作），并受中间缓冲上限约束。
FastResult TryScaledDecode(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, int orientation,
                           std::uint32_t rawW, std::uint32_t rawH, bool sourceHasAlpha,
                           std::uint32_t outW, std::uint32_t outH, std::uint32_t outStride,
                           std::uint8_t* outPixels, const std::atomic<bool>* cancel) {
    const std::uint32_t rawOutW = (orientation >= 5) ? outH : outW;
    const std::uint32_t rawOutH = (orientation >= 5) ? outW : outH;
    const auto cancelled = [cancel]() {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) return FastResult::Cancelled;

    ComPtr<IWICBitmapSourceTransform> transform;
    if (FAILED(frame->QueryInterface(IID_PPV_ARGS(&transform))) || !transform) {
        return FastResult::NotApplicable;
    }
    UINT cw = rawOutW;
    UINT ch = rawOutH;
    if (FAILED(transform->GetClosestSize(&cw, &ch))) return FastResult::NotApplicable;
    if (cw == 0 || ch == 0 || cw < rawOutW || ch < rawOutH || cw > rawW || ch > rawH) {
        return FastResult::NotApplicable;
    }
    const std::uint64_t intermediatePixels = static_cast<std::uint64_t>(cw) * ch;
    if (intermediatePixels >= static_cast<std::uint64_t>(rawW) * rawH) {
        return FastResult::NotApplicable; // 没有比整图更小，快路径没有收益
    }
    if (intermediatePixels > kMaxIntermediatePixels) return FastResult::NotApplicable;

    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
    if (FAILED(transform->GetClosestPixelFormat(&pf)) || IsEqualGUID(pf, GUID_WICPixelFormatUndefined)) {
        return FastResult::NotApplicable;
    }
    UINT bitsPerPixel = 0;
    {
        ComPtr<IWICComponentInfo> component;
        if (FAILED(factory->CreateComponentInfo(pf, &component)) || !component) {
            return FastResult::NotApplicable;
        }
        ComPtr<IWICPixelFormatInfo> formatInfo;
        if (FAILED(component.As(&formatInfo)) || !formatInfo) return FastResult::NotApplicable;
        if (FAILED(formatInfo->GetBitsPerPixel(&bitsPerPixel)) || bitsPerPixel == 0 || bitsPerPixel > 128) {
            return FastResult::NotApplicable;
        }
    }
    const std::uint64_t nativeStride = (static_cast<std::uint64_t>(cw) * bitsPerPixel + 7) / 8;
    const std::uint64_t nativeBytes = nativeStride * ch;
    if (nativeStride > 0xFFFFFFFFull || nativeBytes > 0xFFFFFFFFull ||
        nativeBytes > kMaxIntermediateBytes) {
        return FastResult::NotApplicable;
    }

    std::vector<std::uint8_t> native;
    try {
        native.resize(static_cast<std::size_t>(nativeBytes));
    } catch (const std::bad_alloc&) {
        return FastResult::OutOfMemory;
    } catch (const std::length_error&) {
        return FastResult::OutOfMemory;
    }
    if (cancelled()) return FastResult::Cancelled;
    HRESULT hr = transform->CopyPixels(nullptr, cw, ch, &pf, WICBitmapTransformRotate0,
                                        static_cast<UINT>(nativeStride),
                                        static_cast<UINT>(nativeBytes), native.data());
    if (FAILED(hr)) return FastResult::NotApplicable;
    if (cancelled()) return FastResult::Cancelled;

    ComPtr<IWICBitmap> memoryBitmap;
    hr = factory->CreateBitmapFromMemory(cw, ch, pf, static_cast<UINT>(nativeStride),
                                         static_cast<UINT>(nativeBytes), native.data(), &memoryBitmap);
    if (FAILED(hr) || !memoryBitmap) return FastResult::NotApplicable;

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr) || !converter) return FastResult::NotApplicable;
    hr = converter->Initialize(memoryBitmap.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return FastResult::NotApplicable;
    ComPtr<IWICBitmapSource> current = converter;

    if (cw != rawOutW || ch != rawOutH) {
        ComPtr<IWICBitmapScaler> scaler;
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr) || !scaler) return FastResult::NotApplicable;
        // 预乘数据用线性插值：凸组合保持 RGB<=A，三次插值可能过冲。
        const WICBitmapInterpolationMode mode = sourceHasAlpha
            ? WICBitmapInterpolationModeLinear
            : WICBitmapInterpolationModeHighQualityCubic;
        hr = scaler->Initialize(current.Get(), rawOutW, rawOutH, mode);
        if (FAILED(hr)) {
            hr = scaler->Initialize(current.Get(), rawOutW, rawOutH, WICBitmapInterpolationModeFant);
        }
        if (FAILED(hr)) return FastResult::NotApplicable;
        current = scaler;
    }

    ComPtr<IWICBitmapSource> finalSource;
    if (!ApplyOrientation(factory, current.Get(), orientation, finalSource)) return FastResult::NotApplicable;
    UINT finalW = 0;
    UINT finalH = 0;
    if (FAILED(finalSource->GetSize(&finalW, &finalH)) || finalW != outW || finalH != outH) {
        return FastResult::NotApplicable;
    }
    if (cancelled()) return FastResult::Cancelled;
    const UINT bufferSize = static_cast<UINT>(static_cast<std::uint64_t>(outStride) * outH);
    hr = finalSource->CopyPixels(nullptr, outStride, bufferSize, outPixels);
    if (FAILED(hr)) return FastResult::NotApplicable;
    if (cancelled()) return FastResult::Cancelled;
    return FastResult::Ok;
}

// ---- 头部读取 -------------------------------------------------------------

struct HeaderInfo {
    ImageFormat format = ImageFormat::Unknown;
    std::uint32_t rawWidth = 0;
    std::uint32_t rawHeight = 0;
    std::uint32_t sourceWidth = 0;  // 按 EXIF 转正后的原始像素宽
    std::uint32_t sourceHeight = 0;
    int orientation = 1;
    bool hasAlpha = false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapFrameDecode> frame;
};

bool ReadHeader(const std::wstring& path, bool validateContainer, HeaderInfo& hi, ViewerError& err) {
    FileHandle file;
    DWORD winErr = 0;
    if (!file.Open(path, &winErr)) {
        err = OpenError(winErr, path);
        return false;
    }
    std::uint64_t fileSize = 0;
    if (!file.Size(&fileSize)) {
        err = ReadError(GetLastError(), path);
        return false;
    }
    if (fileSize == 0) {
        err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败", L"文件为空，无法解码。");
        return false;
    }

    std::uint8_t head[kHeadBytes];
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kHeadBytes));
    std::size_t got = 0;
    if (!file.ReadAt(0, head, want, &got) || got != want) {
        err = ReadError(GetLastError(), path);
        return false;
    }
    const ImageFormat format = SniffFormat(head, got);
    if (format == ImageFormat::Other || format == ImageFormat::Unknown) {
        err = MakeError(ViewerError::Code::UnsupportedFormat, L"不支持的图片格式",
                        L"无法识别该文件的内容，它不是受支持的图片格式。");
        return false;
    }

    hi = HeaderInfo{};
    hi.format = format;
    int fallbackOrientation = 0;
    bool pngHasAlpha = false;

    // 先做容器级完整性校验，并顺手取得自研 EXIF 方向作为 WIC 元数据查询的后备。
    if (format == ImageFormat::Png) {
        PngInfo pi;
        InspectPng(file, fileSize, pi);
        if (!pi.valid) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            L"PNG 文件头已损坏，无法解码。");
            return false;
        }
        if (validateContainer && !pi.complete) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            L"PNG 文件不完整或已损坏（缺少完整的 IEND 数据块）。");
            return false;
        }
        fallbackOrientation = pi.exifOrientation;
        pngHasAlpha = pi.HasAlpha();
    } else if (format == ImageFormat::Jpeg) {
        const JpegScan scan = ScanJpeg(file, fileSize, validateContainer);
        if (!scan.ok || (validateContainer && !scan.hasEoi)) {
            err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                            validateContainer
                                ? L"JPEG 文件不完整或已损坏（缺少结束标记 EOI，或文件在扫描数据中被截断）。"
                                : L"JPEG 文件头已损坏，无法解析。");
            return false;
        }
        fallbackOrientation = scan.orientation;
    } else if (format == ImageFormat::Tiff) {
        fallbackOrientation = ReadTiffOrientation(file, fileSize);
    } else if (format == ImageFormat::WebP) {
        fallbackOrientation = ReadWebpOrientation(file, fileSize);
    }

    // WIC：工厂、流、解码器、frame 0。
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(&stream);
    if (FAILED(hr) || !stream) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    hr = stream->InitializeFromFilename(path.c_str(), GENERIC_READ);
    if (FAILED(hr)) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr) || !frame) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    UINT rawW = 0;
    UINT rawH = 0;
    hr = frame->GetSize(&rawW, &rawH);
    if (FAILED(hr)) {
        err = ErrorFromHr(hr, format);
        return false;
    }
    if (rawW == 0 || rawH == 0) {
        err = MakeError(ViewerError::Code::DecodeFailed, L"图片解码失败",
                        L"图片尺寸无效（宽或高为 0）。");
        return false;
    }
    if (rawW > kMaxSourceDimension || rawH > kMaxSourceDimension) {
        err = MakeError(ViewerError::Code::TooLarge, L"图片过大",
                        L"图片尺寸超出可安全处理的上限（" + std::to_wstring(rawW) + L" × " +
                            std::to_wstring(rawH) + L" 像素）。");
        return false;
    }
    WICPixelFormatGUID pixelFormat{};
    (void)frame->GetPixelFormat(&pixelFormat); // 失败时保持零值（未定义），不影响后续

    int orientation = OrientationFromWic(frame.Get(), format);
    if (orientation < 1 || orientation > 8) orientation = fallbackOrientation;
    if (orientation < 1 || orientation > 8) orientation = 1;

    bool hasAlpha = false;
    if (format == ImageFormat::Jpeg) {
        hasAlpha = false; // JPEG 没有 alpha，位图透明通道由 PBGRA 转换补 255
    } else if (format == ImageFormat::Png) {
        hasAlpha = pngHasAlpha || PixelFormatHasAlpha(pixelFormat);
    } else {
        hasAlpha = PixelFormatHasAlpha(pixelFormat);
    }

    hi.format = format;
    hi.rawWidth = rawW;
    hi.rawHeight = rawH;
    hi.orientation = orientation;
    if (orientation >= 5) {
        hi.sourceWidth = rawH;
        hi.sourceHeight = rawW;
    } else {
        hi.sourceWidth = rawW;
        hi.sourceHeight = rawH;
    }
    hi.hasAlpha = hasAlpha;
    hi.factory = factory;
    hi.frame = frame;
    return true;
}

// ---- 输出尺寸规划 ---------------------------------------------------------

struct Dim {
    std::uint32_t w = 0;
    std::uint32_t h = 0;
};

// Fit：在目标框内等比缩小（不放大），再等比压到像素预算内。budget 必须 >= 1。
Dim FitDimensions(std::uint32_t sw, std::uint32_t sh, std::uint32_t tw, std::uint32_t th,
                  std::uint64_t budget) {
    // 不放大：目标框先夹到源尺寸；0 表示该轴不限制。
    const std::uint32_t boxW = (tw == 0 || tw > sw) ? sw : tw;
    const std::uint32_t boxH = (th == 0 || th > sh) ? sh : th;
    std::uint64_t w = 0;
    std::uint64_t h = 0;
    if (static_cast<std::uint64_t>(sw) * boxH <= static_cast<std::uint64_t>(sh) * boxW) {
        h = boxH;
        w = static_cast<std::uint64_t>(sw) * boxH / sh;
        if (w == 0) w = 1;
        if (w > boxW) w = boxW;
    } else {
        w = boxW;
        h = static_cast<std::uint64_t>(sh) * boxW / sw;
        if (h == 0) h = 1;
        if (h > boxH) h = boxH;
    }
    if (w * h > budget) {
        const double factor =
            std::sqrt(static_cast<double>(budget) / (static_cast<double>(w) * static_cast<double>(h)));
        std::uint64_t w2 = static_cast<std::uint64_t>(std::floor(static_cast<double>(w) * factor));
        std::uint64_t h2 = static_cast<std::uint64_t>(std::floor(static_cast<double>(h) * factor));
        if (w2 < 1) w2 = 1;
        if (h2 < 1) h2 = 1;
        while (w2 * h2 > budget) {
            if (w2 >= h2) {
                if (w2 > 1) {
                    --w2;
                } else if (h2 > 1) {
                    --h2;
                } else {
                    break;
                }
            } else {
                if (h2 > 1) {
                    --h2;
                } else if (w2 > 1) {
                    --w2;
                } else {
                    break;
                }
            }
        }
        w = w2;
        h = h2;
    }
    Dim d;
    d.w = static_cast<std::uint32_t>(w);
    d.h = static_cast<std::uint32_t>(h);
    return d;
}

struct DecodePlan {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DecodeQuality quality = DecodeQuality::Fit;
    bool limitedPreview = false;
    bool tooLarge = false;
};

DecodePlan MakePlan(DecodeQuality requested, std::uint32_t sw, std::uint32_t sh, std::uint32_t tw,
                    std::uint32_t th, std::uint64_t maxPixels, bool allowLimitedPreview) {
    const std::uint64_t budget = maxPixels == 0 ? 1 : maxPixels;
    const std::uint64_t fullPixels = static_cast<std::uint64_t>(sw) * sh;
    DecodePlan p;
    if (requested == DecodeQuality::Detail) {
        if (fullPixels <= budget) {
            p.width = sw;
            p.height = sh;
            p.quality = DecodeQuality::Detail;
            p.limitedPreview = false;
            return p;
        }
        if (!allowLimitedPreview) {
            p.tooLarge = true;
            return p;
        }
        // 超出预算：回退为 Fit（先适配目标框，再按预算等比缩小），标记为受限预览。
        const Dim d = FitDimensions(sw, sh, tw, th, budget);
        p.width = d.w;
        p.height = d.h;
        p.quality = DecodeQuality::Fit;
        p.limitedPreview = true;
        return p;
    }
    // Fit 与 Preview 都按 Fit 处理。
    const Dim d = FitDimensions(sw, sh, tw, th, budget);
    p.width = d.w;
    p.height = d.h;
    p.quality = DecodeQuality::Fit;
    p.limitedPreview = false;
    return p;
}

} // namespace

// ---- 公开接口 -------------------------------------------------------------

ImageFormat probeFormat(const std::wstring& path, ViewerError* error) {
    if (error) *error = ViewerError{};
    FileHandle file;
    DWORD winErr = 0;
    if (!file.Open(path, &winErr)) {
        if (error) *error = OpenError(winErr, path);
        return ImageFormat::Unknown;
    }
    std::uint64_t fileSize = 0;
    if (!file.Size(&fileSize)) {
        if (error) *error = ReadError(GetLastError(), path);
        return ImageFormat::Unknown;
    }
    if (fileSize == 0) {
        if (error) {
            *error = MakeError(ViewerError::Code::DecodeFailed, L"无法打开图片",
                               L"文件为空，无法识别图片格式。");
        }
        return ImageFormat::Unknown;
    }
    std::uint8_t head[kHeadBytes];
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(fileSize, kHeadBytes));
    std::size_t got = 0;
    if (!file.ReadAt(0, head, want, &got) || got != want) {
        if (error) *error = ReadError(GetLastError(), path);
        return ImageFormat::Unknown;
    }
    return SniffFormat(head, got);
}

bool readMetadata(const std::wstring& path, ImageMetadata& out, ViewerError* error) {
    if (error) *error = ViewerError{};
    HeaderInfo hi;
    ViewerError err;
    if (!ReadHeader(path, false, hi, err)) {
        if (error) *error = std::move(err);
        return false;
    }
    out = ImageMetadata{};
    out.width = hi.sourceWidth;
    out.height = hi.sourceHeight;
    out.sourceWidth = hi.sourceWidth;
    out.sourceHeight = hi.sourceHeight;
    out.format = hi.format;
    out.orientation = hi.orientation;
    out.hasAlpha = hi.hasAlpha;
    out.limitedPreview = false;
    return true;
}

DecodeOutcome decodeFile(const DecodeOptions& options) {
    const Clock::time_point start = Clock::now();
    DecodeOutcome out;
    Clock::time_point headerEnd = start;
    bool headerDone = false;

    const auto cancelled = [&options]() {
        return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed);
    };
    const auto finishError = [&](ViewerError e) -> DecodeOutcome {
        out.ok = false;
        out.frame = DecodedFrame{};
        out.error = std::move(e);
        const Clock::time_point now = Clock::now();
        out.frame.decodeMs = MsBetween(start, now);
        out.headerMs = headerDone ? MsBetween(start, headerEnd) : out.frame.decodeMs;
        return out;
    };
    const auto finishSuccess = [&]() -> DecodeOutcome {
        out.ok = true;
        out.error = ViewerError{};
        const Clock::time_point now = Clock::now();
        out.frame.decodeMs = MsBetween(start, now);
        out.headerMs = MsBetween(start, headerEnd);
        return out;
    };

    if (cancelled()) return finishError(CancelledError());

    HeaderInfo hi;
    ViewerError headerError;
    if (!ReadHeader(options.path, /*validateContainer=*/true, hi, headerError)) {
        return finishError(std::move(headerError));
    }
    headerEnd = Clock::now();
    headerDone = true;
    if (cancelled()) return finishError(CancelledError());

    const DecodePlan plan =
        MakePlan(options.quality, hi.sourceWidth, hi.sourceHeight, options.targetWidth,
                 options.targetHeight, options.maxOutputPixels, options.allowLimitedPreview);
    if (plan.tooLarge) {
        return finishError(MakeError(
            ViewerError::Code::TooLarge, L"图片过大",
            L"图片像素数超过当前允许的输出上限，且未允许生成受限预览。请允许受限预览或缩小视图尺寸。"));
    }
    const std::uint64_t budget = options.maxOutputPixels == 0 ? 1 : options.maxOutputPixels;
    const std::uint64_t outPixels = static_cast<std::uint64_t>(plan.width) * plan.height;
    if (plan.width == 0 || plan.height == 0 || outPixels == 0 || outPixels > budget) {
        return finishError(OutOfMemoryError()); // 规划结果异常，保险处理
    }
    if (outPixels > std::numeric_limits<std::size_t>::max() / 4) {
        return finishError(OutOfMemoryError());
    }
    const std::uint64_t outBytes = outPixels * 4;
    if (outBytes > 0xFFFFFFFFull) {
        return finishError(MakeError(ViewerError::Code::TooLarge, L"图片过大",
                                     L"解码输出超过单次缓冲上限（4 GiB），无法安全解码。"));
    }
    if (cancelled()) return finishError(CancelledError());

    std::vector<std::uint8_t> pixels;
    try {
        pixels.resize(static_cast<std::size_t>(outBytes));
    } catch (const std::bad_alloc&) {
        return finishError(OutOfMemoryError());
    } catch (const std::length_error&) {
        return finishError(OutOfMemoryError());
    }
    const std::uint32_t stride = plan.width * 4;
    if (cancelled()) return finishError(CancelledError());

    bool decoded = false;
    const bool scaling = plan.width != hi.sourceWidth || plan.height != hi.sourceHeight;
    if (scaling) {
        const FastResult fast = TryScaledDecode(hi.factory.Get(), hi.frame.Get(), hi.orientation,
                                                hi.rawWidth, hi.rawHeight, hi.hasAlpha, plan.width,
                                                plan.height, stride, pixels.data(), options.cancel);
        if (fast == FastResult::Cancelled) return finishError(CancelledError());
        if (fast == FastResult::OutOfMemory) return finishError(OutOfMemoryError());
        decoded = fast == FastResult::Ok;
    }
    if (!decoded) {
        const HRESULT hr = DecodeRobust(hi.factory.Get(), hi.frame.Get(), hi.orientation, plan.width,
                                        plan.height, hi.sourceWidth, hi.sourceHeight, hi.hasAlpha,
                                        stride, pixels.data());
        if (FAILED(hr)) return finishError(ErrorFromHr(hr, hi.format));
    }
    // “拷贝后”检查取消：若已取消则丢弃已解码像素，不能当作成功结果返回。
    if (cancelled()) return finishError(CancelledError());

    out.frame.quality = plan.quality;
    out.frame.meta.width = plan.width;
    out.frame.meta.height = plan.height;
    out.frame.meta.sourceWidth = hi.sourceWidth;
    out.frame.meta.sourceHeight = hi.sourceHeight;
    out.frame.meta.format = hi.format;
    out.frame.meta.orientation = hi.orientation;
    out.frame.meta.hasAlpha = hi.hasAlpha;
    out.frame.meta.limitedPreview = plan.limitedPreview;
    out.frame.stride = stride;
    out.frame.pixels = std::move(pixels);
    out.frame.limitedPreview = plan.limitedPreview;
    return finishSuccess();
}

} // namespace shijing::imaging
